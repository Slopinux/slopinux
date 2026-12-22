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

Floating code (14e, README §13): every program also has a floating section, generated
from a random stream of its own (so the integer part of a program is the same as before
it was added): floating objects of the three types (globals, an array, structure members,
a quarter of them thread-local; locals, parameters), functions with up to 12 parameters of floating and integer types
(more than the eight vector registers; long double ones on the stack) returning a
floating or integer type, statements (assignment, compound assignment, ++, --, if on
floating conditions, loops, calls whose long double result is not used) and
expressions (+ - * /, unary - and +, casts and the usual arithmetic conversions
between every floating and integer type, ?:, comparisons, !, && and ||, and the
builtins isnan, isinf, isfinite, isnormal, signbit, fpclassify, huge_val, inf and nan).
The results are those of IEEE 754 arithmetic in both compilers (C17 Annex F, which both
follow in everything generated here, though neither defines __STDC_IEC_559__ with
-nostdinc; GCC computes float and double with SSE2 and no excess
precision, long double with the x87 unit at 64 bits of precision, rounds to nearest,
contracts no expression with -std=c17 and has no FMA without -mfma; its folding at -O2
is exact). How the rest is kept defined or unobservable:
  - a floating value converted to an integer type other than _Bool goes through a
    helper that converts it only when its integral part is in the type's range
    (compared with exact powers of two), else gives 0;
  - overflow to infinity, division by zero and invalid operations give infinities and
    NaNs (Annex F); exception flags are never read;
  - the sign and payload of a NaN are not specified by C and differ between GCC's
    folding and the hardware: objects are hashed with every NaN replaced by one value,
    and __builtin_signbit is only asked of a value that is not a NaN;
  - the sign of a zero is observed: objects are hashed with a zero's bits and
    __builtin_signbit is asked of zeros too. GCC folds `0.0 - x`, `0.0 + -x`, `-x - -0.0`
    and `0.0 + x * -1.0`, x converted from an integer, into `-x` (even at -O0), which is
    -0.0 for x = 0 where IEEE 754 and C17 F.9.2 give +0.0 (slopcc does; README §13). With
    -frounding-math it does not, so GCC gets that option and the programs hold these forms
    like any other (D-143 choice 13). run/float checks the forms themselves;
  - a division goes through a helper that does not divide by zero (`/=` only when the
    divisor is not zero), so the sign of an infinity does not depend on the sign of a
    zero.

When the outputs differ, the unit is built again by GCC at -O0 with the undefined-
behaviour sanitizer trapping (-fsanitize=undefined,float-cast-overflow). If that build
traps, or its output is not exactly slopcc's, the unit fails. If it agrees with slopcc in
every line, each program on which GCC -O2 differs is looked up in KNOWN_GCC_O2, a table of
(seed, program) pairs: a listed one is printed as a known GCC -O2 disagreement and not
counted, any other fails the unit (D-143 choice 12). The table is empty: the two programs
it held differed under Rosetta only, and not at all since GCC runs with -frounding-math
(README §13 has what is known of them). It stays for the next disagreement that is shown
not to be slopcc's. A sanitizer misses some undefined behaviour (unsequenced side
effects, uninitialised reads, aliasing), which -O2 can expose while slopcc and -O0 agree,
so a disagreement that is not listed has to be looked into before it may be added.
codegen_fuzz_selftest.py checks this decision.

What it does not generate (the run tests, tests/slopcc/run/, cover these by hand):
switch statements have at most five cases from the fixed values {0, 1, 2, 3, -1, 7,
100, 255, -128, 65535}, so the binary search of more than four cases is rarely reached
and never with 64-bit or sparse values; there is no goto, no compound literal, no copy
or value of a structure, no string literal, no pointer arithmetic or pointer
difference, and the only static address constants are `&object` without an offset.
The integer functions have at most nine parameters (so up to three on the stack), the
floating ones up to twelve.

The ABI section (14f, README §14): after each program, a program text of its own
(class AbiSection, its own random stream, its own entry pN_arun and output line aN, so
the programs above are unchanged) with structures of 1 to 4 members (integers of every
type, the three floating types, __int128 and unsigned __int128, arrays, earlier
structures as members), each with a hash function that takes it by value; functions
of up to ten parameters of every type and structure taking and returning structures
and scalars by value, called directly, through function pointers, with structure
results used as arguments of other calls and their members read; variadic functions
reading up to 14 arguments of int, unsigned, long, long long (both signs), double,
long double, both __int128 types and the structures with __builtin_va_arg; and
__int128 arithmetic (+ - * & | ^, shifts by constants of 0 to 127 bits, arithmetic
shifts of signed values, comparisons signed and unsigned, conversions to and from
every integer type). Integer arithmetic is done in unsigned types and converted
(modulo 2^N); floating values reach integers through the f2i helpers. Not generated,
because GCC compiles them into libgcc calls that no Slopinux program may link: __int128
division and remainder, and conversions between __int128 and floating types (the run
test tests/slopcc/run/int128.c.in checks those against reference code).

The atomic section (D-200, README §14): a third text per program (class AtomicSection,
its own random stream, entry pN_xrun, output line xN): objects of every integer type but
_Bool, arrays, structure members and an object pointer, a third of them thread-local,
and 10 to 40 calls of the six __atomic_* builtins with every memory order the analysis
accepts, through names, pointers, subscripts and members; results, expected values
(equal to the object's half the time) and the objects themselves are hashed. One thread
runs it: what the orders and the lock prefix are for is checked by
tests/slopcc/run/atomics.c.in and by test_codegen.py.

Usage: codegen_fuzz.py [PROGRAMS [SEED]]; environment FUZZ_PROGRAMS, FUZZ_SEED.

With FUZZ_OPT_DIFF=1 (make slopcc-codegen-fuzz-opt, 14l, README §18) the oracle is
slopcc itself: each unit is built by slopcc without optimisation and by slopcc -O1 (and
slopcc-ubsan -O1, which must give the same text), and the two programs must print the
same lines and exit with the same status; GCC is not involved, so a program on which
GCC -O2 is known to differ (KNOWN_GCC_O2) is compared like every other. The programs have
the same three sections, so also thread-local and _Atomic objects and the __atomic_*
builtins; besides their results, optkeep.py compares the two assembly texts (the locked
instructions and what stands outside functions) and the two IR dumps (every access with an
order, volatile access, store, call and trap).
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
import limits  # noqa: E402
import optkeep  # noqa: E402

BUILD = os.environ.get("BUILD", os.path.join(ROOT, "build"))
# The slopcc, slopas, slopld and sloparc under test: build/bin's, or stage 2's with
# SLOPCC_TOOLS (14m, make slopcc-stage2-suites); their UBSan builds stay build/bin's.
TOOLS_DIR = os.environ.get("SLOPCC_TOOLS") or os.path.join(BUILD, "bin")
SLOPCC = os.path.join(TOOLS_DIR, "slopcc")
# The optimisation options of every slopcc compile (14l, README §18): `make slopcc-opt-suites`
# runs the suites again with SLOPCC_OPT=-O1.
S_OPT = ["-S"] + shlex.split(os.environ.get("SLOPCC_OPT", ""))
SLOPCC_UBSAN = os.path.join(BUILD, "bin", "slopcc-ubsan")
OPT_DIFF = os.environ.get("FUZZ_OPT_DIFF", "") == "1"
CC = os.environ.get("CC", "gcc")
# -frounding-math: without it GCC folds a constant zero and a negated +0 to -0 (D-143
# choice 13)
CFLAGS = [f for f in shlex.split(os.environ.get("CFLAGS", "-std=c17 -O2 -ffreestanding "
                                                "-fno-builtin -nostdinc -fno-stack-protector "
                                                "-fno-pie -fno-asynchronous-unwind-tables"))
          if f not in ("-MMD", "-MP", "-Werror") and not f.startswith("-W")] + [
              "-w", "-frounding-math"]
LDFLAGS = shlex.split(os.environ.get("LDFLAGS", "-static -no-pie -nostdlib -nostartfiles "
                                     "-nodefaultlibs"))
START = os.environ.get("SLOPLIBC_START", os.path.join(BUILD, "obj", "sloplibc", "arch",
                                                      "x86_64", "start.o"))
LIBC = os.environ.get("SLOPLIBC_LIB", os.path.join(BUILD, "lib", "libsloplibc.a"))
AS = os.environ.get("AS", "as")
# the check build used when GCC -O2 and slopcc disagree (D-143 choice 12)
CHECK_CFLAGS = [f for f in CFLAGS if not f.startswith("-O")] + [
    "-O0", "-fsanitize=undefined,float-cast-overflow", "-fsanitize-undefined-trap-on-error"]
# The GCC -O2 disagreements that are known and were looked into: (seed, program) and what
# is known. Only these may pass on the check build; any other disagreement fails its
# unit. Empty since GCC runs with -frounding-math (D-143 choice 12, README §13).
KNOWN_GCC_O2 = {}
SCRATCH = os.path.join(BUILD, "test", "slopcc", "codegen-fuzz-opt" if OPT_DIFF else "codegen-fuzz")
PER_UNIT = 100
TIMEOUT = limits.limit("slopcc-codegen-fuzz")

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

/* floating values as bits, every NaN as one value */
static unsigned long long hff(float x)
{
    union { float f; unsigned u; } b;

    if (x != x)
        return 1;
    b.f = x;
    return b.u;
}

static unsigned long long hfd(double x)
{
    union { double d; unsigned long long u; } b;

    if (x != x)
        return 1;
    b.d = x;
    return b.u;
}

static unsigned long long hfl(long double x)
{
    union { long double l; struct { unsigned long long sig; unsigned short se; } p; } b;

    if (x != x)
        return 1;
    b.l = x;
    return b.p.sig ^ ((unsigned long long)b.p.se << 40);
}

/* division by a divisor that is not zero */
static float fdiv_f(float a, float b) { return b != 0 ? a / b : a; }
static double fdiv_d(double a, double b) { return b != 0 ? a / b : a; }
static long double fdiv_l(long double a, long double b) { return b != 0 ? a / b : a; }

/* a floating value converted to an integer type when its integral part is in range */
#define F2I(NAME, FT, IT, LO, HI) \
static IT NAME(FT x) { return x > LO && x < HI ? (IT)x : 0; }
#define F2I_ALL(P, IT, LO, HI) \
F2I(f2i_##P##_f, float, IT, LO, HI) \
F2I(f2i_##P##_d, double, IT, LO, HI) \
F2I(f2i_##P##_l, long double, IT, LO, HI)
F2I_ALL(c, char, -129.0, 128.0)
F2I_ALL(sc, signed char, -129.0, 128.0)
F2I_ALL(uc, unsigned char, -1.0, 256.0)
F2I_ALL(s, short, -32769.0, 32768.0)
F2I_ALL(us, unsigned short, -1.0, 65536.0)
F2I_ALL(i, int, -2147483649.0, 2147483648.0)
F2I_ALL(u, unsigned, -1.0, 4294967296.0)
F2I_ALL(l, long, -9223372036854775808.0L - 1, 9223372036854775808.0)
F2I_ALL(ul, unsigned long, -1.0, 18446744073709551616.0)
F2I_ALL(ll, long long, -9223372036854775808.0L - 1, 9223372036854775808.0)
F2I_ALL(ull, unsigned long long, -1.0, 18446744073709551616.0)
"""

FLOAT_TYPES = ["float", "double", "long double"]
FSUFFIX = {"float": "f", "double": "", "long double": "L"}
FHASH = {"float": "hff", "double": "hfd", "long double": "hfl"}
FLETTER = {"float": "f", "double": "d", "long double": "l"}
F2I_PREFIX = {"char": "c", "signed char": "sc", "unsigned char": "uc", "short": "s",
              "unsigned short": "us", "int": "i", "unsigned": "u", "long": "l",
              "unsigned long": "ul", "long long": "ll", "unsigned long long": "ull"}
FRANK = {"float": 0, "double": 1, "long double": 2}


def fcommon(a, b):
    """The usual arithmetic conversions of two types, one of them floating."""
    fa, fb = a in FRANK, b in FRANK
    if fa and fb:
        return a if FRANK[a] >= FRANK[b] else b
    return a if fa else b


def fconst(rng, t):
    """A floating constant of type t (also infinities, NaNs and integer constants)."""
    sfx = FSUFFIX[t]
    k = rng.random()
    if k < 0.04:
        name = {"float": "f", "double": "", "long double": "l"}[t]
        return rng.choice(["__builtin_inf%s()" % name, "__builtin_huge_val%s()" % name,
                           "__builtin_nan%s(\"\")" % name, "(-__builtin_inf%s())" % name])
    if k < 0.3:
        v = rng.choice(["0.0", "-0.0", "1.0", "2.0", "0.5", "0.1", "-1.5", "3.0", "1e10",
                        "-7.25", "1e-5", "255.5", "65535.75", "4294967295.5", "9.2e18",
                        "-9.2e18", "1.8e19"]) + sfx
        return "(%s)" % v if v.startswith("-") else v
    if k < 0.5:
        return "%d.%de%d%s" % (rng.randint(0, 99999), rng.randint(0, 999),
                               rng.randint(-45, 39), sfx)
    if k < 0.6:
        big = {"float": 38, "double": 308, "long double": 4932}[t]
        return "%de%d%s" % (rng.randint(1, 9), rng.choice([big, -big, big - 1, -big - 8,
                                                           big + 1]), sfx)
    if k < 0.75:
        return "0x%x.%xp%d%s" % (rng.randint(0, 4095), rng.randint(0, 0xffffff),
                                 rng.randint(-150, 130), sfx)
    return "(%d.%d%s)" % (rng.randint(-1000, 1000), rng.randint(0, 99), sfx)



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
    def __init__(self, rng, n, frng=None, trng=None):
        self.rng = rng
        self.frng = frng        # the floating section's random stream (None: none)
        self.trng = trng        # which floating objects are thread-local (None: none)
        self.fglobals = []      # (name, type)
        self.farrays = []       # (name, type, size)
        self.fmembers = []      # (name, type)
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
        if env.get("fl") and depth > 0 and rng.random() < 0.25:
            return self.f2int(env, depth)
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
        if self.frng is not None:
            o.append("    h = hmix(h, %sfrun());" % self.p)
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
        if self.frng is not None:
            saved, self.rng = self.rng, self.frng
            self.float_section(pure_funcs, procs)
            self.rng = saved
        self.entry(allf, rec)
        return "\n".join(self.out) + "\n"

    # ------------------------------------------------------ floating section
    def flvalues(self, env):
        """(text, type) of floating objects that may be read or written."""
        out = list(self.fglobals) + list(env["flocals"]) + list(env["fparams"])
        for name, t, size in self.farrays:
            out.append(("%s[IDX & %d]" % (name, size - 1), t))
        for m, t in self.fmembers:
            out.append(("%sfs.%s" % (self.p, m), t))
            out.append(("%sfsp->%s" % (self.p, m), t))
        return out

    def flv(self, env):
        text, t = self.rng.choice(self.flvalues(env))
        if "IDX" in text:
            text = text.replace("IDX", "(%s)" % self.expr(env, 1)[0])
        return text, t

    def fexpr(self, env, depth):
        """A side-effect-free floating expression: (text, type)."""
        rng = self.rng
        if depth <= 0 or rng.random() < 0.25:
            k = rng.random()
            if k < 0.3:
                t = rng.choice(FLOAT_TYPES)
                return fconst(rng, t), t
            if k < 0.4:
                t = rng.choice(FLOAT_TYPES)
                return "((%s)%s)" % (t, self.expr(env, 1)[0]), t
            return self.flv(env)
        k = rng.random()
        if k < 0.4:
            a, ta = self.fexpr(env, depth - 1)
            if rng.random() < 0.25:
                b, tb = self.expr(env, depth - 1)
            else:
                b, tb = self.fexpr(env, depth - 1)
            if rng.random() < 0.5:
                a, ta, b, tb = b, tb, a, ta
            op = rng.choice(["+", "-", "*", "/"])
            t = fcommon(ta, tb)
            if op == "/":
                return "fdiv_%s(%s, %s)" % (FLETTER[t], a, b), t
            return "(%s %s %s)" % (a, op, b), t
        if k < 0.55:
            a, ta = self.fexpr(env, depth - 1)
            return "(%s%s)" % (rng.choice(["-", "+", "-"]), a), ta
        if k < 0.7:
            a, ta = self.fexpr(env, depth - 1)
            t = rng.choice(FLOAT_TYPES)
            return "((%s)%s)" % (t, a), t
        if k < 0.8:
            c = self.fcond(env, depth - 1)
            a, ta = self.fexpr(env, depth - 1)
            b, tb = self.fexpr(env, depth - 1)
            return "(%s ? %s : %s)" % (c, a, b), fcommon(ta, tb)
        if k < 0.9 and env["fpure"]:
            name, rt, params = rng.choice(env["fpure"])
            return "%s(%s)" % (name, ", ".join(self.arg(env, t, depth - 1)
                                               for t in params)), rt
        return self.flv(env)

    def arg(self, env, t, depth):
        """An argument for a parameter of type t (integer ones never get floating
        values: their conversion could be out of range)."""
        if t in FRANK and self.rng.random() < 0.7:
            return self.fexpr(env, depth)[0]
        return self.expr(env, depth)[0]

    def fcond(self, env, depth, as_int=False):
        """A condition from floating values: an int, or (unless as_int) a floating
        value itself."""
        rng = self.rng
        a = self.fexpr(env, depth)[0]
        k = rng.random()
        if k < 0.6:
            b = self.fexpr(env, depth)[0] if rng.random() < 0.8 else self.expr(env, 1)[0]
            return "(%s %s %s)" % (a, rng.choice(["<", "<=", ">", ">=", "==", "!="]), b)
        if k < 0.75:
            return "(!%s)" % a
        if k < 0.9:
            return "(%s %s %s)" % (a, rng.choice(["&&", "||"]),
                                   self.fexpr(env, depth)[0] if rng.random() < 0.5
                                   else self.expr(env, 1)[0])
        return "(!!%s)" % a if as_int else a

    def f2int(self, env, depth):
        """An integer expression computed from floating values: (text, type)."""
        rng = self.rng
        k = rng.random()
        if k < 0.35:
            return self.fcond(env, depth - 1, True), "int"
        if k < 0.65:
            a, ta = self.fexpr(env, depth - 1)
            t = rng.choice(VAR_TYPES)
            return "f2i_%s_%s(%s)" % (F2I_PREFIX[t], FLETTER[ta], a), t
        if k < 0.7:
            return "((_Bool)%s)" % self.fexpr(env, depth - 1)[0], "_Bool"
        a = self.fexpr(env, depth - 1)[0]
        b = rng.choice(["isnan", "isinf", "isfinite", "isnormal", "signbit", "fpclassify"])
        if b == "signbit":
            return "(%s == %s ? __builtin_signbit(%s) != 0 : 7)" % (a, a, a), "int"
        if b == "fpclassify":
            return "__builtin_fpclassify(10, 11, 12, 13, %d, %s)" % (rng.randint(0, 99),
                                                                       a), "int"
        return "(__builtin_%s(%s) != 0)" % (b, a), "int"

    def fstmt(self, env, depth, out, ind):
        rng = self.rng
        pad = "    " * ind
        k = rng.random()
        if depth <= 0 or k < 0.5:
            self.fsimple(env, out, pad)
        elif k < 0.65:
            out.append("%sif (%s) {" % (pad, self.fcond(env, 2)))
            for _ in range(rng.randint(1, 3)):
                self.fstmt(env, depth - 1, out, ind + 1)
            if rng.random() < 0.5:
                out.append("%s} else {" % pad)
                for _ in range(rng.randint(1, 3)):
                    self.fstmt(env, depth - 1, out, ind + 1)
            out.append("%s}" % pad)
        elif k < 0.75:
            ctr = "i%d" % env["nctr"]
            env["nctr"] += 1
            out.append("%sfor (int %s = 0; %s < %d; %s++) {" % (pad, ctr, ctr,
                                                               rng.randint(1, 6), ctr))
            env["counters"].append(ctr)
            for _ in range(rng.randint(1, 3)):
                self.fstmt(env, depth - 1, out, ind + 1)
            env["counters"].pop()
            out.append("%s}" % pad)
        elif k < 0.85:
            self.stmt(env, depth - 1, out, ind)
        else:
            t = rng.choice(FLOAT_TYPES)
            name = "l%d" % env["nlocal"]
            env["nlocal"] += 1
            out.append("%s{" % pad)
            out.append("%s    %s %s = %s;" % (pad, t, name, self.fexpr(env, 2)[0]))
            env["flocals"].append((name, t))
            for _ in range(rng.randint(1, 3)):
                self.fstmt(env, depth - 1, out, ind + 1)
            env["flocals"].pop()
            out.append("%s}" % pad)

    def fsimple(self, env, out, pad):
        rng = self.rng
        k = rng.random()
        if k < 0.15 and env["fprocs"]:
            name, rt, params = rng.choice(env["fprocs"])
            args = ", ".join(self.arg(env, t, 2) for t in params)
            if rt in FRANK and rng.random() < 0.6:
                lv, t = rng.choice(list(self.fglobals) + list(env["flocals"]) or
                                   [self.flv(env)])
                out.append("%s%s = %s(%s);" % (pad, lv, name, args))
            elif rt not in FRANK and self.globals and rng.random() < 0.6:
                lv, t = rng.choice(self.globals)
                out.append("%s%s = %s(%s);" % (pad, lv, name, args))
            else:
                out.append("%s%s(%s);" % (pad, name, args))
            return
        if k < 0.3:
            lv, t, bf = self.target(env)
            out.append("%s%s = %s;" % (pad, lv, self.f2int(env, 3)[0]))
            return
        lv, t = self.flv(env)
        if k < 0.65:
            out.append("%s%s = %s;" % (pad, lv, self.fexpr(env, 3)[0]))
        elif k < 0.9:
            e = self.fexpr(env, 2)[0] if rng.random() < 0.8 else self.expr(env, 2)[0]
            op = rng.choice(["+=", "-=", "*=", "/="])
            if op == "/=":
                out.append("%sif (%s != 0)" % (pad, e))
                pad += "    "
            out.append("%s%s %s %s;" % (pad, lv, op, e))
        else:
            out.append(rng.choice(["%s%s++;", "%s%s--;", "%s++%s;", "%s--%s;"]) % (pad, lv))

    def ffunction(self, idx, env_lists):
        rng = self.rng
        name = self.g("ff%d" % idx)
        rt = rng.choice(FLOAT_TYPES * 3 + VAR_TYPES)
        params = [rng.choice(FLOAT_TYPES * 2 + VAR_TYPES) for _ in range(rng.randint(0, 12))]
        pure = rng.random() < 0.35
        fpure, fprocs, ipure, iprocs = env_lists
        env = {"locals": [], "params": [], "fparams": [], "flocals": [], "arrays": [],
               "counters": [], "nctr": 0, "nlocal": 0, "fl": True, "atomic": set(),
               "pure_funcs": ipure + [f for f in fpure if f[1] not in FRANK],
               "procs": [] if pure else iprocs + [f for f in fprocs if f[1] not in FRANK],
               "fpure": [f for f in fpure if f[1] in FRANK],
               "fprocs": [] if pure else fprocs}
        for i, t in enumerate(params):
            (env["fparams"] if t in FRANK else env["params"]).append(("x%d" % i, t))
        body = ["    unsigned w = %s;" % const(rng, "unsigned")]
        env["locals"].append(("w", "unsigned"))
        for i in range(rng.randint(1, 3)):
            t = rng.choice(FLOAT_TYPES)
            body.append("    %s y%d = %s;" % (t, i, self.fexpr(env, 2)[0]))
            env["flocals"].append(("y%d" % i, t))
        saved = None
        if pure:
            saved = (self.globals, self.arrays, self.members, self.ptrs, self.fglobals,
                     self.farrays, self.fmembers)
            (self.globals, self.arrays, self.members, self.ptrs, self.fglobals,
             self.farrays, self.fmembers) = [], [], [], [], [], [], []
        stmts = []
        for _ in range(rng.randint(1, 6)):
            self.fstmt(env, 3, stmts, 1)
        if pure:
            (self.globals, self.arrays, self.members, self.ptrs, self.fglobals,
             self.farrays, self.fmembers) = saved
        body += stmts
        if rt in FRANK:
            body.append("    return %s;" % self.fexpr(env, 3)[0])
        else:
            body.append("    return %s;" % self.expr(env, 3)[0])
        sig = "static %s %s(%s)" % (rt, name, ", ".join(
            "%s x%d" % (t, i) for i, t in enumerate(params)) or "void")
        self.out.append(sig)
        self.out.append("{")
        self.out.extend(body)
        self.out.append("}")
        return name, rt, params, pure

    def float_section(self, ipure, iprocs):
        rng = self.rng
        o = self.out
        if self.trng is not None:
            for name in ["fv%d" % i for i in range(5)] + ["fa", "fs"]:
                if self.trng.random() < 0.25:
                    self.tls.add(self.g(name))
        for i in range(rng.randint(2, 5)):
            t = rng.choice(FLOAT_TYPES)
            name = self.g("fv%d" % i)
            init = " = %s" % fconst(rng, t) if rng.random() < 0.7 else ""
            o.append("%s %s %s%s;" % (self.storage(name), t, name, init))
            self.fglobals.append((name, t))
        t, n = rng.choice(FLOAT_TYPES), rng.choice([2, 4, 8])
        k = rng.randint(0, n)
        o.append("%s %s %sfa[%d]%s;" % (self.storage(self.p + "fa"), t, self.p, n, " = { %s }" % ", ".join(
            fconst(rng, t) for _ in range(k)) if k else ""))
        self.farrays.append((self.p + "fa", t, n))
        o.append("struct %sfs {" % self.p)
        vals = []
        for i in range(rng.randint(2, 5)):
            if rng.random() < 0.3:
                o.append("    char c%d;" % i)
            t = rng.choice(FLOAT_TYPES)
            o.append("    %s m%d;" % (t, i))
            self.fmembers.append(("m%d" % i, t))
            vals.append(".m%d = %s" % (i, fconst(rng, t)))
        o.append("};")
        tls = self.p + "fs" in self.tls
        o.append("%s struct %sfs %sfs = { %s };" % (self.storage(self.p + "fs"), self.p, self.p,
                                                    ", ".join(vals)))
        o.append("static struct %sfs *%sfsp%s;" % (self.p, self.p,
                                                   "" if tls else " = &%sfs" % self.p))
        fpure, fprocs, allf = [], [], []
        for i in range(rng.randint(1, 4)):
            f = self.ffunction(i, (list(fpure), list(fprocs), ipure, iprocs))
            allf.append(f)
            (fpure if f[3] else fprocs).append(f[:3])
        o.append("static unsigned long long %sfrun(void)" % self.p)
        o.append("{")
        o.append("    unsigned long long h = 0;")
        o.append("    struct %sfs copy;" % self.p)
        if tls:
            o.append("    %sfsp = &%sfs;" % (self.p, self.p))
        for name, rt, params, _ in allf[-3:]:
            args = ", ".join(fconst(rng, t) if t in FRANK else const(rng, t) for t in params)
            if rt in FRANK:
                o.append("    h = hmix(h, %s(%s(%s)));" % (FHASH[rt], name, args))
            else:
                o.append("    h = hmix(h, (unsigned long long)%s(%s));" % (name, args))
            if rt == "long double":
                o.append("    %s(%s);" % (name, args))
        o.append("    copy = %sfs;" % self.p)
        for name, t in self.fglobals:
            o.append("    h = hmix(h, %s(%s));" % (FHASH[t], name))
        name, t, n = self.farrays[0]
        for i in range(n):
            o.append("    h = hmix(h, %s(%s[%d]));" % (FHASH[t], name, i))
        for m, t in self.fmembers:
            o.append("    h = hmix(h, %s(copy.%s));" % (FHASH[t], m))
        o.append("    return h;")
        o.append("}")


# ---------------------------------------------------------------------------
# The ABI section (14f, README §14): structures by value, __int128 and variadic calls.
# Generated from a random stream of its own and emitted as a separate program text
# after each program (its own entry pN_arun, its own output line aN), so the programs
# above are exactly what they were before it was added.

AITY = VAR_TYPES
AQTY = ["__int128", "unsigned __int128"]
AF2I = {"char": "c", "signed char": "sc", "unsigned char": "uc", "short": "s",
        "unsigned short": "us", "int": "i", "unsigned": "u", "long": "l",
        "unsigned long": "ul", "long long": "ll", "unsigned long long": "ull"}
AVARIADIC = ["int", "unsigned", "long", "unsigned long", "long long", "unsigned long long",
             "double", "long double"] + AQTY


class AbiSection:
    def __init__(self, rng, n):
        self.rng = rng
        self.p = "p%d_a" % n
        self.structs = []   # (name, [(member, type, count)]) type: scalar or struct name
        self.funcs = []     # (name, return type, [param types])
        self.vfuncs = []    # (name, [variadic types])
        self.out = []

    def kind(self, t):
        if t in AQTY:
            return "q"
        if t in FRANK:
            return "f"
        if t in T:
            return "i"
        return "s"

    def stype(self, name):
        return "struct %s" % name

    def spell(self, t):
        return self.stype(t) if self.kind(t) == "s" else t

    def members(self, name):
        return next(m for n, m in self.structs if n == name)

    def flatten(self, t, path):
        """(path, scalar type) of every scalar in an object of type t at path."""
        if self.kind(t) != "s":
            return [(path, t)]
        out = []
        for m, mt, count in self.members(t):
            if count:
                for k in range(count):
                    out += self.flatten(mt, "%s.%s[%d]" % (path, m, k))
            else:
                out += self.flatten(mt, "%s.%s" % (path, m))
        return out

    # ------------------------------------------------------------- constants
    def qconst(self, t):
        rng = self.rng
        v = rng.choice([0, 1, (1 << 64) - 1, 1 << 64, (1 << 127), (1 << 128) - 1,
                        rng.getrandbits(128), rng.getrandbits(70), rng.getrandbits(20)])
        return "((%s)(((unsigned __int128)0x%xull << 64) | 0x%xull))" % (
            t, v >> 64, v & ((1 << 64) - 1))

    def aconst(self, t):
        k = self.kind(t)
        if k == "q":
            return self.qconst(t)
        if k == "f":
            return fconst(self.rng, t)
        if k == "i":
            return const(self.rng, t)
        parts = []
        for m, mt, count in self.members(t):
            if count:
                parts.append("{ %s }" % ", ".join(self.aconst(mt) for _ in range(count)))
            else:
                parts.append(self.aconst(mt))
        return "{ %s }" % ", ".join(parts)

    # ----------------------------------------------------------- expressions
    def as_u64(self, path, t):
        k = self.kind(t)
        if k == "f":
            return "f2i_ull_%s(%s)" % (FLETTER[t], path)
        return "(unsigned long long)%s" % path

    def as_u128(self, path, t):
        if self.kind(t) == "f":
            return "(unsigned __int128)f2i_ull_%s(%s)" % (FLETTER[t], path)
        return "(unsigned __int128)%s" % path

    def as_float(self, path, t, ft):
        k = self.kind(t)
        if k == "f":
            return path
        if k == "q":
            return "(%s)(long long)%s" % (ft, path)
        return "(%s)%s" % (ft, path)

    def gen(self, t, srcs):
        """An expression of scalar type t from the scalar objects srcs, defined in C."""
        rng = self.rng
        (p1, t1), (p2, t2) = rng.choice(srcs), rng.choice(srcs)
        k = self.kind(t)
        if k == "f":
            return "(%s)(%s %s %s)" % (t, self.as_float(p1, t1, t), rng.choice("+-*"),
                                       self.as_float(p2, t2, t))
        if k == "i":
            if rng.random() < 0.2:
                return "(%s)((__int128)%s %s (__int128)%s)" % (
                    t, self.as_u128(p1, t1), rng.choice(["<", "<=", ">", ">=", "==", "!="]),
                    self.as_u128(p2, t2))
            return "(%s)(%s %s %s)" % (t, self.as_u64(p1, t1), rng.choice("+-*^|&"),
                                       self.as_u64(p2, t2))
        r = rng.random()
        if r < 0.15:
            return "(%s)(%s << %d)" % (t, self.as_u128(p1, t1), rng.randint(0, 127))
        if r < 0.3:
            return "(%s)((__int128)%s >> %d)" % (t, self.as_u128(p1, t1), rng.randint(0, 127))
        if r < 0.4:
            return "(%s)(%s >> %d)" % (t, self.as_u128(p1, t1), rng.randint(0, 127))
        if r < 0.5:
            return "(%s)(%s %s %s)" % (t, self.as_u128(p1, t1),
                                       rng.choice(["<", ">=", "==", "!="]),
                                       self.as_u128(p2, t2))
        return "(%s)(%s %s %s)" % (t, self.as_u128(p1, t1), rng.choice("+-*^|&"),
                                   self.as_u128(p2, t2))

    def fold(self, e, t):
        """e (of scalar type t) combined with the parameter hash hh."""
        k = self.kind(t)
        if k == "f":
            return "(%s)(%s + (%s)(hh & 0xffff))" % (t, e, t)
        if k == "q":
            return "(%s)((unsigned __int128)%s ^ ((unsigned __int128)hh << 32))" % (t, e)
        return "(%s)((unsigned long long)%s ^ hh)" % (t, e)

    def hash_of(self, path, t):
        k = self.kind(t)
        if k == "s":
            return "%sh_%s(%s)" % (self.p, t, path)
        if k == "f":
            return "%s(%s)" % (FHASH[t], path)
        if k == "q":
            return "%shq(%s)" % (self.p, path)
        return "(unsigned long long)%s" % path

    # ----------------------------------------------------------- definitions
    def make_structs(self):
        rng = self.rng
        o = self.out
        for i in range(rng.randint(1, 4)):
            name = "%ss%d" % (self.p, i)
            ms = []
            for j in range(rng.randint(1, 4)):
                r = rng.random()
                if r < 0.35:
                    t = rng.choice(AITY)
                elif r < 0.7:
                    t = rng.choice(FLOAT_TYPES)
                elif r < 0.82:
                    t = rng.choice(AQTY)
                elif self.structs:
                    t = rng.choice(self.structs)[0]
                else:
                    t = "int"
                ms.append(("m%d" % j, t, rng.choice([0, 0, 0, 2, 3])))
            self.structs.append((name, ms))
            o.append("struct %s {" % name)
            for m, t, count in ms:
                o.append("    %s %s%s;" % (self.spell(t), m, "[%d]" % count if count else ""))
            o.append("};")
            # the hash of a structure, which takes it by value
            o.append("static unsigned long long %sh_%s(struct %s v)" % (self.p, name, name))
            o.append("{")
            o.append("    unsigned long long h = %d;" % i)
            for path, t in self.flatten(name, "v"):
                o.append("    h = hmix(h, %s);" % self.hash_of(path, t))
            o.append("    return h;")
            o.append("}")

    def all_types(self):
        return AITY + FLOAT_TYPES + AQTY + [n for n, _ in self.structs] * 3

    def make_func(self, i):
        rng = self.rng
        o = self.out
        name = "%sf%d" % (self.p, i)
        params = [rng.choice(self.all_types()) for _ in range(rng.randint(1, 10))]
        ret = rng.choice(self.all_types())
        o.append("static %s %s(%s)" % (self.spell(ret), name, ", ".join(
            "%s x%d" % (self.spell(t), k) for k, t in enumerate(params))))
        o.append("{")
        srcs = []
        for k, t in enumerate(params):
            srcs += self.flatten(t, "x%d" % k)
        # every argument reaches the result: a hash of all of them is folded into it
        o.append("    unsigned long long hh = %d;" % i)
        for k, t in enumerate(params):
            o.append("    hh = hmix(hh, %s);" % self.hash_of("x%d" % k, t))
        if self.kind(ret) == "s":
            same = [k for k, t in enumerate(params) if t == ret]
            if same and rng.random() < 0.7:
                o.append("    struct %s r = x%d;" % (ret, rng.choice(same)))
            else:
                o.append("    struct %s r = %s;" % (ret, self.aconst(ret)))
            for path, t in self.flatten(ret, "r"):
                if rng.random() < 0.6:
                    o.append("    %s = %s;" % (path, self.gen(t, srcs)))
            path, t = rng.choice(self.flatten(ret, "r"))
            o.append("    %s = %s;" % (path, self.fold(path, t)))
            o.append("    return r;")
        else:
            o.append("    return %s;" % self.fold(self.gen(ret, srcs), ret))
        o.append("}")
        self.funcs.append((name, ret, params))

    def make_vfunc(self, i):
        rng = self.rng
        o = self.out
        name = "%sv%d" % (self.p, i)
        vt = [rng.choice(AVARIADIC + [n for n, _ in self.structs] * 2)
              for _ in range(rng.randint(1, 14))]
        o.append("static unsigned long long %s(int n, ...)" % name)
        o.append("{")
        o.append("    __builtin_va_list ap;")
        o.append("    unsigned long long h = (unsigned long long)n;")
        o.append("    __builtin_va_start(ap, n);")
        for t in vt:
            o.append("    h = hmix(h, %s);" % self.hash_of("__builtin_va_arg(ap, %s)" %
                                                         self.spell(t), t))
        o.append("    __builtin_va_end(ap);")
        o.append("    return h;")
        o.append("}")
        self.vfuncs.append((name, vt))

    # ----------------------------------------------------------------- entry
    def arg(self, t, locs):
        rng = self.rng
        same = [n for n, lt in locs if lt == t]
        if self.kind(t) == "s":
            r = rng.random()
            if same and r < 0.6:
                return rng.choice(same)
            calls = [f for f in self.funcs if f[1] == t]
            if calls and r < 0.8:
                f = rng.choice(calls)
                return "%s(%s)" % (f[0], ", ".join(self.arg(pt, locs) for pt in f[2]))
            return "(struct %s)%s" % (t, self.aconst(t))
        if same and rng.random() < 0.5:
            return rng.choice(same)
        return self.aconst(t)

    def entry(self):
        rng = self.rng
        o = self.out
        o.append("unsigned long long %srun(void)" % self.p)
        o.append("{")
        o.append("    unsigned long long h = 0x9e3779b97f4a7c15ull;")
        locs = []
        for k, t in enumerate([n for n, _ in self.structs] + AQTY + ["double", "int"]):
            o.append("    %s l%d = %s;" % (self.spell(t), k, self.aconst(t)))
            locs.append(("l%d" % k, t))
        srcs = []
        for n, t in locs:
            srcs += self.flatten(t, n)
        for _ in range(rng.randint(4, 14)):
            r = rng.random()
            if r < 0.4 and self.funcs:
                name, ret, params = rng.choice(self.funcs)
                args = ", ".join(self.arg(t, locs) for t in params)
                dst = [n for n, t in locs if t == ret]
                if rng.random() < 0.25:
                    o.append("    {")
                    o.append("        %s (*fp)(%s) = %s;" % (self.spell(ret), ", ".join(
                        self.spell(t) for t in params), name))
                    call = "fp(%s)" % args
                    pad = "        "
                else:
                    call = "%s(%s)" % (name, args)
                    pad = "    "
                if dst and rng.random() < 0.7:
                    d = rng.choice(dst)
                    o.append("%s%s = %s;" % (pad, d, call))
                    o.append("%sh = hmix(h, %s);" % (pad, self.hash_of(d, ret)))
                elif self.kind(ret) == "s" and rng.random() < 0.5:
                    path, t = rng.choice(self.flatten(ret, ""))
                    o.append("%sh = hmix(h, %s);" % (pad, self.hash_of(call + path, t)))
                else:
                    o.append("%sh = hmix(h, %s);" % (pad, self.hash_of(call, ret)))
                if pad != "    ":
                    o.append("    }")
            elif r < 0.65 and self.vfuncs:
                name, vt = rng.choice(self.vfuncs)
                o.append("    h = hmix(h, %s(%d%s));" % (name, len(vt), "".join(
                    ", " + self.arg(t, locs) for t in vt)))
            else:
                path, t = rng.choice(srcs)
                o.append("    %s = %s;" % (path, self.gen(t, srcs)))
        for n, t in locs:
            o.append("    h = hmix(h, %s);" % self.hash_of(n, t))
        o.append("    return h;")
        o.append("}")

    def generate(self):
        self.out.append("static unsigned long long %shq(unsigned __int128 x)" % self.p)
        self.out.append("{")
        self.out.append("    return (unsigned long long)x ^ (unsigned long long)(x >> 64) * 3;")
        self.out.append("}")
        self.make_structs()
        for i in range(self.rng.randint(1, 5)):
            self.make_func(i)
        for i in range(self.rng.randint(0, 3)):
            self.make_vfunc(i)
        self.entry()
        return "\n".join(self.out) + "\n"


class AtomicSection:
    CAS_ORDERS = [("RELAXED", "RELAXED"), ("ACQUIRE", "RELAXED"), ("ACQUIRE", "ACQUIRE"),
                  ("RELEASE", "RELAXED"), ("ACQ_REL", "RELAXED"), ("ACQ_REL", "ACQUIRE")]

    def __init__(self, rng, n):
        self.rng = rng
        self.p = "p%d_x" % n
        self.objects = []       # (lvalue, type)
        self.out = []

    def value(self, fetch=False):
        """An operand: unsigned arithmetic, so no overflow is undefined; the builtin
        converts it to the object's type (modulo 2^N). For add_fetch and sub_fetch an
        object is read as volatile: GCC 16.2.1 -O2 reads the operand of
        `__atomic_add_fetch(&c, c, ...)` again after the lock xadd and adds the new value,
        for c of 1, 2, 4 and 8 bytes; sub_fetch did not show it (README §14)."""
        rng = self.rng
        k = rng.random()
        if k < 0.4:
            return const(rng, rng.choice(VAR_TYPES))
        if k < 0.6:
            return "r"
        if k < 0.8:
            return "(r ^ %s)" % const(rng, "unsigned long")
        lv, t = rng.choice(self.objects)
        return "(r * 3 + %s)" % ("*(volatile %s *)&%s" % (t, lv) if fetch else lv)

    def operation(self):
        rng = self.rng
        lv, t = rng.choice(self.objects)
        p = "&" + lv if rng.random() < 0.6 else "(%sid(&%s) ? &%s : 0)" % (self.p, lv, lv)
        rmw = rng.choice(["RELAXED", "ACQUIRE", "RELEASE", "ACQ_REL"])
        k = rng.random()
        o = self.out
        if k < 0.15:
            o.append("    r = __atomic_load_n(%s, __ATOMIC_%s);" %
                     (p, rng.choice(["RELAXED", "ACQUIRE"])))
        elif k < 0.3:
            o.append("    __atomic_store_n(%s, %s, __ATOMIC_%s);" %
                     (p, self.value(), rng.choice(["RELAXED", "RELEASE"])))
        elif k < 0.45:
            o.append("    r = __atomic_exchange_n(%s, %s, __ATOMIC_%s);" % (p, self.value(), rmw))
        elif k < 0.75:
            call = "__atomic_%s_fetch(%s, %s, __ATOMIC_%s)" % (rng.choice(["add", "sub"]), p,
                                                               self.value(True), rmw)
            o.append("    %s%s;" % ("r = " if rng.random() < 0.8 else "(void)", call))
        else:
            new = self.value()
            o.append("    { %s e = %s;" % (t, lv if rng.random() < 0.5 else self.value()))
            o.append("      if (__atomic_compare_exchange_n(%s, &e, %s, 0, __ATOMIC_%s, "
                     "__ATOMIC_%s))" % ((p, new) + rng.choice(self.CAS_ORDERS)))
            o.append("          h = hmix(h, 1);")
            o.append("      r = e; }")
        o.append("    h = hmix(h, r);")

    def generate(self):
        rng = self.rng
        o = self.out

        def storage():
            return "static _Thread_local" if rng.random() < 0.33 else "static"

        for i in range(rng.randint(2, 5)):
            t = rng.choice(VAR_TYPES)
            o.append("%s %s %sg%d = %s;" % (storage(), t, self.p, i, const(rng, t)))
            self.objects.append(("%sg%d" % (self.p, i), t))
        t, n = rng.choice(VAR_TYPES), rng.randint(2, 5)
        o.append("%s %s %sa[%d];" % (storage(), t, self.p, n))
        self.objects += [("%sa[%d]" % (self.p, i), t) for i in range(n)]
        members = [(rng.choice(VAR_TYPES), "m%d" % i) for i in range(rng.randint(2, 5))]
        o.append("%s struct { %s } %ss;" % (storage(), " ".join("%s %s;" % m for m in members),
                                           self.p))
        self.objects += [("%ss.%s" % (self.p, m), t) for t, m in members]
        o.append("%s int *%sq;" % (storage(), self.p))
        o.append("static int %sid(const void *p) { return p != 0; }" % self.p)
        o.append("static unsigned long long %srun(void)" % self.p)
        o.append("{")
        o.append("    static int two[2];")
        o.append("    unsigned long long h = 0, r = %s;" % const(rng, "unsigned long"))
        o.append("    int *was = 0;")
        for i in range(rng.randint(10, 40)):
            self.operation()
        o.append("    __atomic_store_n(&%sq, &two[r & 1], __ATOMIC_RELEASE);" % self.p)
        o.append("    h = hmix(h, __atomic_compare_exchange_n(&%sq, &was, &two[1], 0, "
                 "__ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE));" % self.p)
        o.append("    h = hmix(h, (unsigned long long)(was - two));")
        o.append("    h = hmix(h, (unsigned long long)(__atomic_exchange_n(&%sq, 0, "
                 "__ATOMIC_RELAXED) - two));" % self.p)
        for lv, t in self.objects:
            o.append("    h = hmix(h, (unsigned long long)%s);" % lv)
        o.append("    return h;")
        o.append("}")
        return "\n".join(o) + "\n"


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
        frng = random.Random(seed * 1000003 + n + 0xf10a7)
        trng = random.Random(seed * 1000003 + n + 0x715)
        parts.append(Prog(rng, n, frng, trng).generate())
        parts.append(AbiSection(random.Random(seed * 1000003 + n + 0xab114f), n).generate())
        parts.append(AtomicSection(random.Random(seed * 1000003 + n + 0xa70311c), n).generate())
    parts.append("int main(void)\n{")
    for n in range(first, first + count):
        parts.append("    p_x(\"p%d\", p%d_run());" % (n, n))
        parts.append("    p_x(\"a%d\", p%d_arun());" % (n, n))
        parts.append("    p_x(\"x%d\", p%d_xrun());" % (n, n))
    parts.append("    return 0;\n}\n")
    return "\n".join(parts)


def known_gcc_o2(seed, name):
    """What KNOWN_GCC_O2 says of the program printed as name ("p629"), or None."""
    if name[:1] != "p" or not name[1:].isdigit():
        return None
    return KNOWN_GCC_O2.get((seed, int(name[1:])))


def build_unit(seed, first, count):
    """Builds and runs one translation unit; (error text or None, lines, notes)."""
    src = os.path.join(SCRATCH, "u%d.c" % first)
    with open(src, "w") as f:
        f.write(unit(seed, first, count))
    lines = sum(1 for _ in open(src))
    base = os.path.join(SCRATCH, "u%d" % first)
    inc = ["-I", "sloplibc/include", "-I", "sloplibc/arch/x86_64", "-I", "tests/slopcc/run"]
    rc, so, se = run([SLOPCC, *S_OPT] + inc + ["-o", base + ".s", src])
    if rc != 0:
        return "slopcc -S: status %d\n%s" % (rc, se.decode("utf-8", "replace")), lines, []
    rc, so, se = run([SLOPCC_UBSAN, *S_OPT] + inc + ["-o", base + ".u.s", src])
    if rc != 0:
        return "slopcc-ubsan -S: status %d\n%s" % (rc, se.decode("utf-8", "replace")), lines, []
    if open(base + ".s", "rb").read() != open(base + ".u.s", "rb").read():
        return "slopcc and slopcc-ubsan give different assembly", lines, []
    rc, so, se = run([AS, "--64", "-o", base + ".o", base + ".s"])
    if rc != 0:
        return "as: status %d\n%s" % (rc, se.decode("utf-8", "replace")), lines, []
    rc, so, se = run([CC] + CFLAGS + inc + ["-x", "c", "-c", "-o", base + ".g.o", src])
    if rc != 0:
        return "%s: status %d\n%s" % (CC, rc, se.decode("utf-8", "replace")), lines, []
    outs = []
    for obj, exe in ((base + ".o", base + "-slopcc"), (base + ".g.o", base + "-gcc")):
        rc, so, se = run([CC] + LDFLAGS + ["-o", exe, START, obj, LIBC])
        if rc != 0:
            return ("link %s: status %d\n%s" % (exe, rc, se.decode("utf-8", "replace")), lines,
                    [])
        rc, so, se = run([exe], timeout=60)
        if rc == childrun.TIMED_OUT:
            return ("%s: %s" % (os.path.basename(exe), se.decode("utf-8", "replace")),
                    lines, [])
        outs.append((rc, so))
    if outs[1][0] != 0:
        return "the GCC build exits with status %d" % outs[1][0], lines, []
    notes = []
    if outs[0] != outs[1]:
        a = outs[0][1].decode().splitlines()
        g = outs[1][1].decode().splitlines()
        report = ("slopcc build: status %d, GCC build: status %d, %d and %d lines\n" %
                  (outs[0][0], outs[1][0], len(a), len(g)) +
                  "".join("  slopcc %s / gcc %s\n" % (x, y) for x, y in zip(a, g) if x != y))
        # GCC -O0 with the undefined-behaviour sanitizer, trapping (D-143 choice 12)
        rc, so, se = run([CC] + CHECK_CFLAGS + inc + ["-x", "c", "-c", "-o", base + ".c.o", src])
        if rc != 0:
            return report + "GCC -O0 check build: status %d\n%s" % (
                rc, se.decode("utf-8", "replace")), lines, []
        rc, so, se = run([CC] + LDFLAGS + ["-o", base + "-check", START, base + ".c.o", LIBC])
        if rc != 0:
            return report + "link of the check build: status %d" % rc, lines, []
        rc, so, se = run([base + "-check"], timeout=60)
        if rc == childrun.TIMED_OUT:
            return report + ("%s: %s" % (os.path.basename(base + "-check"),
                                         se.decode("utf-8", "replace"))), lines, []
        if rc != 0:
            return report + ("GCC -O0 -fsanitize=undefined exits with status %d: undefined "
                             "behaviour in the generated program\n" % rc), lines, []
        if (rc, so) != outs[0]:
            return report + "GCC -O0 -fsanitize=undefined also differs from slopcc\n", lines, []
        names = [y.split("=")[0] for x, y in zip(a, g) if x != y]
        unlisted = [m for m in names if known_gcc_o2(seed, m) is None]
        if unlisted or len(a) != len(g):
            return report + ("GCC -O2 differs from slopcc and from the sanitized GCC -O0 "
                             "build, which agree, on programs not in KNOWN_GCC_O2: %s\n" %
                             (", ".join(unlisted) or "different numbers of lines")), lines, []
        notes = ["%s (seed %d, %s): %s" % (m, seed, src, known_gcc_o2(seed, m))
                 for m in names]
        return None, lines, notes
    for p in (src, base + ".s", base + ".u.s", base + ".o", base + ".g.o", base + "-slopcc",
              base + "-gcc"):
        os.unlink(p)
    return None, lines, notes


def build_unit_opt_diff(seed, first, count):
    """FUZZ_OPT_DIFF: slopcc -O1 against slopcc unoptimised; (error text or None, lines,
    notes)."""
    src = os.path.join(SCRATCH, "u%d.c" % first)
    with open(src, "w") as f:
        f.write(unit(seed, first, count))
    lines = sum(1 for _ in open(src))
    base = os.path.join(SCRATCH, "u%d" % first)
    inc = ["-I", "sloplibc/include", "-I", "sloplibc/arch/x86_64", "-I", "tests/slopcc/run"]
    builds = (("O0", SLOPCC, ["-S"]), ("O1", SLOPCC, ["-S", "-O1"]),
              ("O1u", SLOPCC_UBSAN, ["-S", "-O1"]))
    for tag, binary, opts in builds:
        rc, so, se = run([binary] + opts + inc + ["-o", "%s.%s.s" % (base, tag), src])
        if rc != 0:
            return "%s %s: status %d\n%s" % (binary, " ".join(opts), rc,
                                             se.decode("utf-8", "replace")), lines, []
    if open(base + ".O1.s", "rb").read() != open(base + ".O1u.s", "rb").read():
        return "slopcc -O1 and slopcc-ubsan -O1 give different assembly", lines, []
    texts = [open("%s.%s.s" % (base, tag)).read() for tag in ("O0", "O1")]
    touched = optkeep.asm(*texts)
    if not touched:
        dumps = [run([SLOPCC, "--dump-ir"] + opts + inc + [src])[1].decode()
                 for opts in ([], ["-O1"])]
        touched = optkeep.ir(*dumps)
    if touched:
        return "-O1 changes what it may not:\n" + "\n".join(touched[:5]), lines, []
    outs = []
    for tag in ("O0", "O1"):
        rc, so, se = run([AS, "--64", "-o", "%s.%s.o" % (base, tag), "%s.%s.s" % (base, tag)])
        if rc != 0:
            return "as (%s): status %d\n%s" % (tag, rc, se.decode("utf-8", "replace")), lines, []
        exe = "%s-%s" % (base, tag)
        rc, so, se = run([CC] + LDFLAGS + ["-o", exe, START, "%s.%s.o" % (base, tag), LIBC])
        if rc != 0:
            return "link %s: status %d\n%s" % (exe, rc, se.decode("utf-8", "replace")), lines, []
        rc, so, se = run([exe], timeout=60)
        if rc == childrun.TIMED_OUT:
            return ("%s: %s" % (os.path.basename(exe), se.decode("utf-8", "replace")),
                    lines, [])
        outs.append((rc, so))
    if outs[0][0] != 0:
        return "the unoptimised slopcc build exits with status %d" % outs[0][0], lines, []
    if outs[0] != outs[1]:
        a = outs[0][1].decode().splitlines()
        o = outs[1][1].decode().splitlines()
        return ("unoptimised: status %d, -O1: status %d, %d and %d lines\n" %
                (outs[0][0], outs[1][0], len(a), len(o)) +
                "".join("  -O0 %s / -O1 %s\n" % (x, y) for x, y in zip(a, o) if x != y),
                lines, [])
    for tag in ("O0", "O1", "O1u"):
        os.unlink("%s.%s.s" % (base, tag))
    for tag in ("O0", "O1"):
        os.unlink("%s.%s.o" % (base, tag))
        os.unlink("%s-%s" % (base, tag))
    os.unlink(src)
    return None, lines, []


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
    disagreements = []
    with concurrent.futures.ThreadPoolExecutor(max_workers=jobs) as pool:
        builder = build_unit_opt_diff if OPT_DIFF else build_unit
        results = pool.map(lambda u: builder(seed, u[0], u[1]), units)
        for (first, count), (err, n, notes) in zip(units, results):
            lines += n
            disagreements += notes
            if err is not None:
                failures += 1
                print("slopcc-codegen-fuzz: FAIL: programs %d-%d (seed %d, %s)" %
                      (first, first + count - 1, seed, os.path.join(SCRATCH, "u%d.c" % first)))
                print("    " + err[:3000].replace("\n", "\n    "))
    took = time.time() - start
    for d in disagreements:
        print("slopcc-codegen-fuzz: known GCC -O2 disagreement, not counted: " + d)
    if failures:
        print("slopcc-codegen-fuzz: FAIL (%d of %d translation units; seed %d)" %
              (failures, len(units), seed))
        return 1
    if OPT_DIFF:
        print("slopcc-codegen-fuzz: PASS (FUZZ_OPT_DIFF: %d programs, seed %d, in %d "
              "translation units of %d lines in all; slopcc -O1 and slopcc unoptimised agree, "
              "slopcc-ubsan -O1 gives the same text; %d jobs, %.0f s)" %
              (total, seed, len(units), lines, jobs, took))
        return 0
    print("slopcc-codegen-fuzz: PASS (%d programs, seed %d, in %d translation units of %d lines "
          "in all; slopcc, slopcc-ubsan and GCC agree%s; %d jobs, %.0f s)" %
          (total, seed, len(units), lines,
           "" if not disagreements else
           ", except on %d program(s) of KNOWN_GCC_O2 listed above, where the sanitized GCC "
           "-O0 build agrees" % len(disagreements),
           jobs, took))
    return 0


if __name__ == "__main__":
    sys.exit(main())
